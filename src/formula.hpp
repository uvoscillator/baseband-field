// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// A small formula language evaluated for all lines of the spectrum at once. No Rack dependencies.
#pragma once
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include "dsp_iq.hpp"

namespace iq { inline namespace baseband {

struct Picture;
float pictureAt(const Picture* p, float x, float v);

struct Formula {
	static const int MAX = 512, DEPTH = 24;
	enum Op { NUM, VAR, NEG, NOT, ADD, SUB, MUL, DIV, MOD, POW, LT, GT, LE, GE, EQ, NE, BAND, BOR, AND, OR, SEL,
		SIN, COS, TAN, TANH, ABS, FLOOR, CEIL, ROUND, FRAC, SQRT, EXP, LOG, SQ, TRI, SAW, RAND, SIGN,
		MIN, MAX_, STEP, PULSE, ATAN2, NOISE, PIC, CLAMP, MIX };
	enum Var { X, T, A, B, P, Y, N, COUNT, F, VARS };
	struct Code { Op op; float v; };
	std::vector<Code> loud, bend;   // "loudness ; bend"
	std::string error;
	int errorAt = 0;

	/** Everything a formula may see. x, n and f differ from line to line. */
	struct Frame {
		float scalar[VARS];
		const float *x, *n, *f;
		const Picture* picture;
	};

	bool compile(const std::string& text) {
		s = text.c_str();
		pos = 0;
		error = "";
		loud.clear();
		bend.clear();
		out = &loud;
		level = 0;
		skip();
		if (!s[pos]) return fail("empty formula");
		ternary();
		if (error.empty() && take(";")) {
			skip();
			if (s[pos]) { out = &bend; level = 0; ternary(); }
		}
		skip();
		if (error.empty() && s[pos]) fail(surprise());
		return error.empty();
	}

	static float fold(float v) { return (v == v && v - v == 0.f) ? v : 0.f; }
	static float hash(int a, int b) {
		uint32_t h = uint32_t(a) * 374761393u + uint32_t(b) * 668265263u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return float((h ^ (h >> 16)) & 0xFFFFFF) * (1.f / 16777215.f);
	}
	static float noise(float x, float y) {
		x = std::max(-1e6f, std::min(1e6f, x));
		y = std::max(-1e6f, std::min(1e6f, y));
		float fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy;
		int i = int(fx), j = int(fy);
		u = u * u * (3.f - 2.f * u);
		v = v * v * (3.f - 2.f * v);
		float a = hash(i, j), b = hash(i + 1, j), c = hash(i, j + 1), d = hash(i + 1, j + 1);
		return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
	}

	/** Results land in dst[0..n). `st` is scratch of DEPTH * MAX floats. */
	static void run(const std::vector<Code>& code, const Frame& f, int n, float* st, float* dst) {
		int sp = -1;
		for (const Code& c : code) {
			float* t = st + (sp < 0 ? 0 : sp) * MAX;   // top of the stack
			float* l = t - MAX;                        // below it
			float* m = l - MAX;
			#define EACH(expr) for (int k = 0; k < n; k++) { expr; } break;
			switch (c.op) {
				case NUM: sp++; t = st + sp * MAX; EACH(t[k] = c.v)
				case VAR: {
					sp++;
					t = st + sp * MAX;
					int v = int(c.v);
					const float* src = v == X ? f.x : v == N ? f.n : v == F ? f.f : NULL;
					if (src) memcpy(t, src, sizeof(float) * n);
					else for (int k = 0; k < n; k++) t[k] = f.scalar[v];
					break;
				}
				case NEG: EACH(t[k] = -t[k])
				case NOT: EACH(t[k] = t[k] == 0.f ? 1.f : 0.f)
				case SIN: EACH(t[k] = wave(t[k] * float(0.5 / PI) - 0.25f))
				case COS: EACH(t[k] = wave(t[k] * float(0.5 / PI)))
				case TAN: EACH(t[k] = std::tan(t[k]))
				case TANH: EACH(t[k] = std::tanh(t[k]))
				case ABS: EACH(t[k] = std::fabs(t[k]))
				case FLOOR: EACH(t[k] = std::floor(t[k]))
				case CEIL: EACH(t[k] = std::ceil(t[k]))
				case ROUND: EACH(t[k] = std::floor(t[k] + 0.5f))
				case FRAC: EACH(t[k] = t[k] - std::floor(t[k]))
				case SQRT: EACH(t[k] = std::sqrt(std::max(t[k], 0.f)))
				case EXP: EACH(t[k] = std::exp(std::min(t[k], 60.f)))
				case LOG: EACH(t[k] = std::log(std::max(t[k], 1e-20f)))
				case SQ: EACH(t[k] = wave(t[k] * float(0.5 / PI) - 0.25f) >= 0.f ? 1.f : -1.f)
				case TRI: EACH(float q = t[k] * float(0.5 / PI) + 0.25f; q -= std::floor(q); t[k] = 1.f - 4.f * std::fabs(q - 0.5f))
				case SAW: EACH(float q = t[k] * float(0.5 / PI) + 0.5f; t[k] = 2.f * (q - std::floor(q)) - 1.f)
				case RAND: EACH(t[k] = hash(toInt(std::floor(t[k])), 77))
				case SIGN: EACH(t[k] = float(t[k] > 0.f) - float(t[k] < 0.f))
				case ADD: sp--; EACH(l[k] += t[k])
				case SUB: sp--; EACH(l[k] -= t[k])
				case MUL: sp--; EACH(l[k] *= t[k])
				case DIV: sp--; EACH(l[k] = t[k] == 0.f ? 0.f : l[k] / t[k])
				case MOD: sp--; EACH(l[k] = t[k] == 0.f ? 0.f : l[k] - t[k] * std::floor(l[k] / t[k]))
				case POW: sp--; power(l, t, n); break;
				case LT: sp--; EACH(l[k] = float(l[k] < t[k]))
				case GT: sp--; EACH(l[k] = float(l[k] > t[k]))
				case LE: sp--; EACH(l[k] = float(l[k] <= t[k]))
				case GE: sp--; EACH(l[k] = float(l[k] >= t[k]))
				case EQ: sp--; EACH(l[k] = float(l[k] == t[k]))
				case NE: sp--; EACH(l[k] = float(l[k] != t[k]))
				case BAND: sp--; EACH(l[k] = float(toInt(l[k]) & toInt(t[k])))
				case BOR: sp--; EACH(l[k] = float(toInt(l[k]) | toInt(t[k])))
				case AND: sp--; EACH(l[k] = float(l[k] != 0.f && t[k] != 0.f))
				case OR: sp--; EACH(l[k] = float(l[k] != 0.f || t[k] != 0.f))
				case MIN: sp--; EACH(l[k] = std::min(l[k], t[k]))
				case MAX_: sp--; EACH(l[k] = std::max(l[k], t[k]))
				case STEP: sp--; EACH(l[k] = float(t[k] >= l[k]))
				case PULSE: sp--; EACH(float q = l[k] / std::max(std::fabs(t[k]), 1e-6f); l[k] = std::exp(-q * q))
				case ATAN2: sp--; EACH(l[k] = std::atan2(l[k], t[k]))
				case NOISE: sp--; EACH(l[k] = noise(l[k], t[k]))
				case PIC: sp--; EACH(l[k] = pictureAt(f.picture, l[k], t[k]))
				case CLAMP: sp -= 2; EACH(m[k] = std::min(std::max(m[k], l[k]), t[k]))
				case MIX: sp -= 2; EACH(m[k] += (l[k] - m[k]) * t[k])
				case SEL: sp -= 2; EACH(m[k] = m[k] != 0.f ? l[k] : t[k])
			}
			#undef EACH
		}
		for (int k = 0; k < n; k++) dst[k] = st[k];
	}

private:
	const char* s = "";
	int pos = 0, level = 0, nesting = 0;
	std::vector<Code>* out = NULL;

	static int toInt(float v) { return v > 2e9f ? 2000000000 : v < -2e9f ? -2000000000 : int(v); }
	/** cos(2 pi q), good to 1e-6 and easy to vectorize. */
	static float wave(float q) {
		q = std::fabs(q - std::floor(q + 0.5f));             // 0..0.5
		float a = (0.25f - q) * float(2 * PI), z = a * a;    // sine of -pi/2..pi/2
		return a * (1.f + z * (-1.f / 6 + z * (1.f / 120 + z * (-1.f / 5040 + z * (1.f / 362880 - z * (1.f / 39916800))))));
	}
	static void power(float* l, const float* t, int n) {
		bool same = true;
		for (int k = 1; k < n; k++) same = same && t[k] == t[0];
		if (same && t[0] == 2.f) { for (int k = 0; k < n; k++) l[k] *= l[k]; return; }
		if (same && t[0] == 1.f) return;
		for (int k = 0; k < n; k++) l[k] = std::pow(l[k], t[k]);  // non-numbers are dropped at the end
	}

	/** A Cyrillic x looks just like the Latin one, so say what is wrong. */
	std::string surprise() const {
		if ((unsigned char) s[pos] >= 0x80) return "only Latin letters: switch the keyboard";
		return std::string("did not expect '") + s[pos] + "'";
	}
	bool fail(const std::string& e) { if (error.empty()) { error = e; errorAt = pos; } return false; }
	void skip() { while (s[pos] && std::isspace((unsigned char) s[pos])) pos++; }
	bool take(const char* w) {
		skip();
		size_t n = strlen(w);
		if (strncmp(s + pos, w, n)) return false;
		pos += int(n);
		return true;
	}
	void emit(Op op, float v, int change) {
		out->push_back(Code{op, v});
		level += change;
		if (level > DEPTH - 1 || out->size() > 400) fail("formula is too long");
	}
	void ternary() {
		if (++nesting > 60) { fail("too many brackets"); nesting--; return; }
		binary(0);
		if (error.empty() && take("?")) {
			ternary();
			if (!take(":")) fail("':' is missing");
			else { ternary(); emit(SEL, 0, -2); }
		}
		nesting--;
	}
	/** Loosest first. */
	void binary(int rank) {
		struct B { const char* w; Op op; int rank; };
		static const B ops[] = {{"||", OR, 0}, {"&&", AND, 1}, {"|", BOR, 2}, {"&", BAND, 3}, {"==", EQ, 4}, {"!=", NE, 4}, {"<=", LE, 5}, {">=", GE, 5}, {"<", LT, 5}, {">", GT, 5}, {"+", ADD, 6}, {"-", SUB, 6}, {"*", MUL, 7}, {"/", DIV, 7}, {"%", MOD, 7}};
		if (rank > 7) { unary(); return; }
		binary(rank + 1);
		while (error.empty()) {
			skip();
			bool found = false;
			for (const B& b : ops) {
				if (b.rank != rank || strncmp(s + pos, b.w, strlen(b.w))) continue;
				if (!strcmp(b.w, "|") && s[pos + 1] == '|') continue;
				if (!strcmp(b.w, "&") && s[pos + 1] == '&') continue;
				pos += int(strlen(b.w));
				binary(rank + 1);
				if (error.empty()) emit(b.op, 0, -1);
				found = true;
				break;
			}
			// 30x, 2sin(t), (a+1)(x-1): multiplication without a sign
			if (!found && rank == 7 && (std::isalnum((unsigned char) s[pos]) || s[pos] == '(' || s[pos] == '.')) {
				binary(8);
				if (error.empty()) emit(MUL, 0, -1);
				found = true;
			}
			if (!found) break;
		}
	}
	void unary() {
		if (++nesting > 60) { fail("too many brackets"); nesting--; return; }
		skip();
		if (s[pos] == '-') { pos++; unary(); emit(NEG, 0, 0); }
		else if (s[pos] == '+') { pos++; unary(); }
		else if (s[pos] == '!' && s[pos + 1] != '=') { pos++; unary(); emit(NOT, 0, 0); }
		else {
			atom();
			if (error.empty() && take("^")) { unary(); emit(POW, 0, -1); }
		}
		nesting--;
	}
	void atom() {
		if (!error.empty()) return;
		skip();
		char c = s[pos];
		if (c == '(') {
			pos++;
			ternary();
			if (error.empty() && !take(")")) fail("')' is missing");
			return;
		}
		if (std::isdigit((unsigned char) c) || c == '.') {
			// own parser: strtod depends on the system language and would eat the e of 2exp(x)
			double v = 0, k = 1;
			bool any = false;
			while (std::isdigit((unsigned char) s[pos])) { v = v * 10 + (s[pos++] - '0'); any = true; }
			if (s[pos] == '.') { pos++; while (std::isdigit((unsigned char) s[pos])) { k *= 0.1; v += k * (s[pos++] - '0'); any = true; } }
			if (!any) { fail("a number was expected"); return; }
			emit(NUM, float(v), 1);
			return;
		}
		if (std::isalpha((unsigned char) c)) {
			int from = pos;
			while (std::isalnum((unsigned char) s[pos])) pos++;
			word(std::string(s + from, size_t(pos - from)), from);
			return;
		}
		fail(c ? surprise() : "formula is not finished");
	}
	void word(const std::string& w, int from) {
		static const struct { const char* w; Var v; } vars[] = {{"x", X}, {"t", T}, {"a", A}, {"b", B}, {"p", P}, {"y", Y}, {"n", N}, {"N", COUNT}, {"f", F}};
		for (auto& v : vars) if (w == v.w) { emit(VAR, float(v.v), 1); return; }
		if (w == "pi") { emit(NUM, float(PI), 1); return; }
		static const struct { const char* w; Op op; int args; } fun[] = {
			{"sin", SIN, 1}, {"cos", COS, 1}, {"tan", TAN, 1}, {"tanh", TANH, 1}, {"abs", ABS, 1}, {"floor", FLOOR, 1}, {"ceil", CEIL, 1}, {"round", ROUND, 1},
			{"frac", FRAC, 1}, {"sqrt", SQRT, 1}, {"exp", EXP, 1}, {"log", LOG, 1}, {"sq", SQ, 1}, {"tri", TRI, 1}, {"saw", SAW, 1}, {"rand", RAND, 1}, {"sign", SIGN, 1},
			{"min", MIN, 2}, {"max", MAX_, 2}, {"step", STEP, 2}, {"pulse", PULSE, 2}, {"atan", ATAN2, 2}, {"pow", POW, 2}, {"mod", MOD, 2}, {"noise", NOISE, 2}, {"pic", PIC, 2},
			{"clamp", CLAMP, 3}, {"mix", MIX, 3}};
		for (auto& f : fun) {
			if (w != f.w) continue;
			if (!take("(")) { fail(w + " needs brackets"); return; }
			for (int k = 0; k < f.args; k++) {
				if (k && !take(",")) { fail(w + " needs " + std::to_string(f.args) + " values"); return; }
				ternary();
				if (!error.empty()) return;
			}
			if (!take(")")) { fail("')' is missing"); return; }
			emit(f.op, 0, 1 - f.args);
			return;
		}
		pos = from;
		fail("unknown word: " + w);
	}
};

}}  // namespace iq::baseband
