// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// IQ math. No Rack dependencies, plain C++11, portable to STM32.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace iq { inline namespace baseband {

static const double PI = 3.14159265358979323846;

struct Cx {
	float i, q;
	Cx() : i(0.f), q(0.f) {}
	Cx(float i, float q) : i(i), q(q) {}
};
inline Cx mul(Cx a, Cx b) { return Cx(a.i * b.i - a.q * b.q, a.i * b.q + a.q * b.i); }
inline Cx mulConj(Cx a, Cx b) { return Cx(a.i * b.i + a.q * b.q, a.q * b.i - a.i * b.q); }

/** Quadrature oscillator. Negative frequency = phase runs backwards. */
struct Quad {
	double phase = 0.0;  // turns, 0..1
	Cx step(double freq, double fs) {
		double d = freq / fs;
		d = std::max(-0.5, std::min(0.5, d));
		phase += d;
		phase -= std::floor(phase);
		float a = float(phase * 2.0 * PI);
		return Cx(std::cos(a), std::sin(a));
	}
};

/** Butterworth lowpass of order 2*S, same coefficients for I and Q.
	State-variable sections: they stay calm when the cutoff is modulated, unlike plain biquads. */
template <int S> struct Lowpass {
	struct State { double s1 = 0, s2 = 0; };
	double a1[S], a2[S], a3[S];
	State si[S], sq[S];
	Lowpass() { set(1000, 48000); }
	void set(double fc, double fs) {
		fc = std::max(5.0, std::min(fc, 0.45 * fs));
		double g = std::tan(PI * fc / fs);
		for (int n = 0; n < S; n++) {
			double k = 2.0 * std::cos(PI * (2 * n + 1) / (4.0 * S));
			a1[n] = 1.0 / (1.0 + g * (g + k));
			a2[n] = g * a1[n];
			a3[n] = g * a2[n];
		}
	}
	double run(State* s, double x) {
		for (int n = 0; n < S; n++) {
			double v3 = x - s[n].s2;
			double v1 = a1[n] * s[n].s1 + a2[n] * v3;
			double v2 = s[n].s2 + a2[n] * s[n].s1 + a3[n] * v3;
			s[n].s1 = 2.0 * v1 - s[n].s1;
			s[n].s2 = 2.0 * v2 - s[n].s2;
			x = v2;
		}
		return x;
	}
	Cx step(Cx x) { return Cx(float(run(si, x.i)), float(run(sq, x.q))); }
	float stepReal(float x) { return float(run(si, x)); }
	void reset() { for (int n = 0; n < S; n++) si[n] = sq[n] = State(); }
};

/** Butterworth highpass of order 2*S for audio, same structure. */
template <int S> struct Highpass {
	double k[S], a1[S], a2[S], a3[S], s1[S], s2[S];
	Highpass() { reset(); set(20, 48000); }
	void reset() { for (int n = 0; n < S; n++) s1[n] = s2[n] = 0.0; }
	void set(double fc, double fs) {
		double g = std::tan(PI * std::max(5.0, std::min(fc, 0.45 * fs)) / fs);
		for (int n = 0; n < S; n++) {
			k[n] = 2.0 * std::cos(PI * (2 * n + 1) / (4.0 * S));
			a1[n] = 1.0 / (1.0 + g * (g + k[n]));
			a2[n] = g * a1[n];
			a3[n] = g * a2[n];
		}
	}
	float step(float in) {
		double x = in;
		for (int n = 0; n < S; n++) {
			double v3 = x - s2[n];
			double v1 = a1[n] * s1[n] + a2[n] * v3;
			double v2 = s2[n] + a2[n] * s1[n] + a3[n] * v3;
			s1[n] = 2.0 * v1 - s1[n];
			s2[n] = 2.0 * v2 - s2[n];
			x = x - k[n] * v1 - v2;
		}
		return float(x);
	}
};

/** Window filter around 0 Hz + demodulator. Input full scale = 1. */
struct Detector {
	enum Mode { AM, FM, USB, LSB };
	Mode mode = AM;
	double fs = 48000, bw = 10000, shift = 0;
	Lowpass<8> win;   // 96 dB/oct: keeps the opposite sideband out
	Lowpass<4> post;
	Highpass<2> low;
	Quad rot;
	Cx prev;
	float avg = 0.f, peak = 0.f, dcX = 0.f, dcY = 0.f, level = 0.f, sq = 0.f;
	bool open = false;
	Cx window;      // filtered IQ
	float audio = 0.f;
	float levelDb = -120.f;
	float kAvg = 0, kAtt = 0, kRel = 0, kLevel = 0, kSq = 0, kDc = 0;

	/** windowShift moves the window off the carrier; lowCut and highCut trim the sound after detection. Hz. */
	void configure(Mode m, double bandwidth, double sampleRate, double windowShift = 0, double lowCut = 20, double highCut = 15000) {
		mode = m; bw = bandwidth; fs = sampleRate; shift = windowShift;
		win.set(0.5 * bw, fs);
		// AM and SSB audio is as wide as the window; FM audio is limited to 15 kHz
		double audioMax = (m == AM) ? 0.5 * bw : (m == FM) ? 0.7 * bw : bw;
		post.set(std::min(highCut, audioMax), fs);
		low.set(lowCut, fs);
		kAvg = coef(0.15); kAtt = coef(0.002); kRel = coef(0.5);
		kLevel = coef(0.005); kSq = coef(0.003);
		kDc = float(std::exp(-2.0 * PI * 20.0 / fs));
	}
	void recover() {
		win.reset(); post.reset(); low.reset();
		avg = peak = level = dcX = dcY = audio = 0.f;
		prev = window = Cx();
	}
	float coef(double t) const { return float(1.0 - std::exp(-1.0 / (t * fs))); }

	void step(Cx x, float squelchDb) {
		double c = (mode == USB) ? 0.5 * bw + 150.0 : (mode == LSB) ? -0.5 * bw - 150.0 : 0.0;
		c += shift;
		if (c != 0.0) {
			// Weaver method: move the wanted sideband's middle to 0, filter, move back
			Cx r = rot.step(c, fs);
			window = mul(win.step(mulConj(x, r)), r);
		}
		else {
			window = win.step(x);
		}
		float mag = std::sqrt(window.i * window.i + window.q * window.q);
		level += (mag - level) * kLevel;
		levelDb = 20.f * std::log10(level + 1e-6f);
		if (levelDb > squelchDb) open = true;
		else if (levelDb < squelchDb - 3.f) open = false;

		const float floorLevel = 3e-4f;  // automatic gain stops here (about -70 dB)
		float a;
		if (mode == AM) {
			avg += (mag - avg) * kAvg;
			a = (mag - avg) / std::max(avg, floorLevel);
		}
		else if (mode == FM) {
			Cx d = mulConj(window, prev);
			a = (d.i == 0.f && d.q == 0.f) ? 0.f
				: float(std::atan2(d.q, d.i) * fs / (2.0 * PI) / (0.5 * bw));
		}
		else {
			peak += (mag - peak) * (mag > peak ? kAtt : kRel);
			a = window.i / std::max(peak, floorLevel);
		}
		prev = window;
		a = std::max(-1.5f, std::min(1.5f, a));
		a = low.step(post.stepReal(a));
		if (!std::isfinite(a) || !std::isfinite(mag)) { recover(); return; }
		dcY = a - dcX + kDc * dcY;
		dcX = a;
		sq += ((open ? 1.f : 0.f) - sq) * kSq;
		audio = dcY * sq;
	}
};

/** Windowed-sinc resampler for complex signals. 64 taps when upsampling. */
struct Resampler {
	int taps = 0, phases = 256, pos = 0;
	double ratio = 1.0, frac = 0.0;  // ratio = input frames per output frame
	std::vector<float> table, bufI, bufQ;

	static double bessel0(double x) {
		double s = 1, t = 1;
		for (int k = 1; k < 40; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
		return s;
	}
	void configure(double inRate, double outRate) {
		ratio = inRate / outRate;
		double r = std::min(1.0, outRate / inRate);
		taps = 2 * int(std::ceil(32.0 / r));
		double fc = (r < 1.0) ? 0.5 * r * 0.95 : 0.5;  // cycles per input frame
		table.assign(size_t(taps) * (phases + 1), 0.f);
		double half = taps / 2.0, beta = 8.0, i0 = bessel0(beta);
		for (int p = 0; p <= phases; p++) {
			double f = double(p) / phases, sum = 0;
			std::vector<double> h(taps);
			for (int n = 0; n < taps; n++) {
				double t = n - (taps / 2 - 1) - f;
				double u = t / half;
				double w = (std::fabs(u) < 1.0) ? bessel0(beta * std::sqrt(1.0 - u * u)) / i0 : 0.0;
				double s = (std::fabs(t) < 1e-9) ? 2.0 * fc : std::sin(2.0 * PI * fc * t) / (PI * t);
				h[n] = s * w;
				sum += h[n];
			}
			for (int n = 0; n < taps; n++) table[size_t(p) * taps + n] = float(h[n] / sum);
		}
		bufI.assign(2 * taps, 0.f);
		bufQ.assign(2 * taps, 0.f);
		pos = 0;
		frac = 0.0;
	}
	void push(Cx x) {
		bufI[pos] = bufI[pos + taps] = x.i;
		bufQ[pos] = bufQ[pos + taps] = x.q;
		if (++pos == taps) pos = 0;
	}
	/** `next()` must return the next input frame. */
	template <class F> Cx step(F next) {
		frac += ratio;
		while (frac >= 1.0) { push(next()); frac -= 1.0; }
		double fp = frac * phases;
		int p = std::min(int(fp), phases - 1);
		float m = float(fp - p);
		const float* a = &table[size_t(p) * taps];
		const float* b = a + taps;
		const float* x = &bufI[pos];
		const float* y = &bufQ[pos];
		float si = 0.f, sq = 0.f;
		for (int n = 0; n < taps; n++) {
			float c = a[n] + m * (b[n] - a[n]);
			si += c * x[n];
			sq += c * y[n];
		}
		return Cx(si, sq);
	}
};

/** In-place radix-2 complex FFT with a Hann window. Output: power, 0 Hz in the middle, full-scale tone = 1. */
struct Spectrum {
	int n = 0;
	std::vector<Cx> tw, x;
	std::vector<float> win;
	std::vector<int> rev;
	void setSize(int size) {
		if (size == n) return;
		n = size;
		tw.resize(n / 2); x.resize(n); win.resize(n); rev.resize(n);
		for (int k = 0; k < n / 2; k++) tw[k] = Cx(float(std::cos(2 * PI * k / n)), float(-std::sin(2 * PI * k / n)));
		for (int k = 0; k < n; k++) win[k] = float((1.0 - std::cos(2 * PI * k / n)) / n);  // sums to 1
		int bits = 0;
		while ((1 << bits) < n) bits++;
		for (int k = 0; k < n; k++) {
			int r = 0;
			for (int b = 0; b < bits; b++) if (k >> b & 1) r |= 1 << (bits - 1 - b);
			rev[k] = r;
		}
	}
	/** Fill x[rev[k]] = sample * win[k] through load(), then add(). */
	void load(int k, Cx v) { x[rev[k]] = Cx(v.i * win[k], v.q * win[k]); }
	void add(std::vector<float>& power, float weight) {
		for (int len = 2; len <= n; len <<= 1) {
			int half = len / 2, st = n / len;
			for (int a = 0; a < n; a += len)
				for (int k = 0; k < half; k++) {
					Cx u = x[a + k], v = mul(x[a + k + half], tw[k * st]);
					x[a + k] = Cx(u.i + v.i, u.q + v.q);
					x[a + k + half] = Cx(u.i - v.i, u.q - v.q);
				}
		}
		for (int k = 0; k < n; k++) {
			Cx v = x[(k + n / 2) & (n - 1)];
			power[k] += weight * (v.i * v.i + v.q * v.q);
		}
	}
};

/** Level of whatever sits within +-width/2 of a frequency. */
struct Probe {
	Quad lo;
	Lowpass<4> lp;
	double fs = 48000;
	float level = 0.f, k = 0.f, levelDb = -120.f;
	bool open = false;
	void configure(double width, double sampleRate) {
		fs = sampleRate;
		lp.set(0.5 * width, fs);
		k = float(1.0 - std::exp(-1.0 / (0.005 * fs)));
	}
	void step(Cx x, double freq, float thresholdDb) {
		Cx w = lp.step(mulConj(x, lo.step(freq, fs)));
		level += (std::sqrt(w.i * w.i + w.q * w.q) - level) * k;
		levelDb = 20.f * std::log10(level + 1e-6f);
		if (levelDb > thresholdDb) open = true;
		else if (levelDb < thresholdDb - 3.f) open = false;
	}
};

/** Built-in test ether: AM at -60 kHz, FM at +40 kHz, USB at +100 kHz, faint noise. */
struct TestEther {
	Quad am, fm, usbA, usbB;
	double t = 0;
	uint32_t seed = 1;
	float noise() { seed = seed * 1664525u + 1013904223u; return int32_t(seed) * (1.f / 2147483648.f); }
	Cx step(double fs) {
		t += 1.0 / fs;
		if (t >= 60.0) t -= 60.0;
		static const double notes[8] = {220, 275, 330, 440, 412.5, 330, 275, 247.5};
		double note = notes[int(t * 2.0) % 8];
		double beat = t * 2.0 - std::floor(t * 2.0);
		float m = float(0.7 * std::exp(-3.0 * beat) * std::sin(2 * PI * note * t));
		Cx a = am.step(-60000, fs);
		Cx f = fm.step(40000 + 4000 * std::sin(2 * PI * (3 + 2 * std::sin(2 * PI * 0.1 * t)) * 110 * t), fs);
		Cx u = usbA.step(100700, fs), v = usbB.step(101100, fs);
		float key = (std::fmod(t, 1.5) < 0.9) ? 0.08f : 0.f;
		float ga = 0.15f * (1.f + m);
		return Cx(ga * a.i + 0.2f * f.i + key * (u.i + v.i) + 0.002f * noise(),
			ga * a.q + 0.2f * f.q + key * (u.q + v.q) + 0.002f * noise());
	}
};

}}  // namespace iq::baseband
