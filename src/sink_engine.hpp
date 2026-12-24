// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Takes IQ out of the program: WAV file, Red Pitaya over the network, FL2000 through a local port.
// No Rack dependencies. All blocking work happens on a thread of its own.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <arpa/inet.h>
#include <csignal>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#include "osc_engine.hpp"

namespace iq { inline namespace baseband {

/** ×10 interpolation to 10 MS/s, shift to the carrier, real part, signed bytes. */
struct ByteCarrier {
	static const int UP = 10, TAPS = 20;
	std::vector<float> h, bi, bq;  // h[phase * TAPS + n]
	int pos = 0;
	double phase = 0.0, inc = -1.0;
	static const int BLK = 250;
	float rc[BLK], rs[BLK];
	ByteCarrier() : h(UP * TAPS), bi(2 * TAPS, 0.f), bq(2 * TAPS, 0.f) {
		// passband to 0.35, stopband from 0.65 of the 1 MS/s input rate
		int N = UP * TAPS;
		std::vector<double> p(N);
		double sum = 0;
		for (int n = 0; n < N; n++) {
			double t = (n - 0.5 * (N - 1)) / UP, u = 2.0 * n / (N - 1) - 1.0;
			double w = Resampler::bessel0(8.0 * std::sqrt(std::max(0.0, 1.0 - u * u))) / Resampler::bessel0(8.0);
			p[n] = w * (std::fabs(t) < 1e-9 ? 1.0 : std::sin(PI * t) / (PI * t));
			sum += p[n];
		}
		for (int ph = 0; ph < UP; ph++) for (int n = 0; n < TAPS; n++)
			h[ph * TAPS + n] = float(p[(TAPS - 1 - n) * UP + ph] * UP / sum);
	}
	void setFreq(double hz) {
		double i = hz / 10e6;
		if (i == inc) return;
		inc = i;
		for (int k = 0; k < BLK; k++) {
			double t = inc * k;
			rc[k] = float(std::cos(2 * PI * t));
			rs[k] = float(std::sin(2 * PI * t));
		}
	}
	/** `count` input frames (multiple of 25) make count * 10 bytes. Returns the number of clipped samples. */
	int run(const Cx* x, int count, int8_t* out) {
		int clipped = 0;
		float yi[BLK], yq[BLK];
		for (int b = 0; b < count; b += BLK / UP) {
			for (int k = 0; k < BLK / UP; k++) {
				bi[pos] = bi[pos + TAPS] = x[b + k].i;
				bq[pos] = bq[pos + TAPS] = x[b + k].q;
				if (++pos == TAPS) pos = 0;
				for (int ph = 0; ph < UP; ph++) {
					const float* c = &h[ph * TAPS];
					const float* pi = &bi[pos];
					const float* pq = &bq[pos];
					float si = 0.f, sq = 0.f;
					for (int n = 0; n < TAPS; n++) { si += c[n] * pi[n]; sq += c[n] * pq[n]; }
					yi[k * UP + ph] = si;
					yq[k * UP + ph] = sq;
				}
			}
			float c0 = float(std::cos(2 * PI * phase)), s0 = float(std::sin(2 * PI * phase));
			for (int k = 0; k < BLK; k++) {
				float c = c0 * rc[k] - s0 * rs[k], s = c0 * rs[k] + s0 * rc[k];
				float v = 127.f * (yi[k] * c - yq[k] * s);
				clipped += (v > 127.f) | (v < -127.f);
				v = std::max(-127.f, std::min(127.f, v));
				out[k] = int8_t(v + (v < 0.f ? -0.5f : 0.5f));
			}
			out += BLK;
			phase += inc * BLK;
			phase -= std::floor(phase);
		}
		return clipped;
	}
};

class SinkEngine {
public:
	enum Target { FILE_WAV, FL2000, RED_PITAYA };
	enum State { IDLE, WAITING, RUNNING, STOPPING, FAILED };
	static const int FL2K_PORT = 45200;

	// set before start()
	Target target = FL2000;
	std::string folder, host;
	int fileRate = 333333, outputs = 1;  // outputs: bit 0 = OUT1, bit 1 = OUT2
	int rpPort = 1001, fl2kPort = FL2K_PORT;
	// may change while running
	std::atomic<double> center{2.1e6};
	std::atomic<float> level{0.77f};
	std::atomic<bool> limiter{true};
	std::atomic<float> engineRate{48000.f};
	// readable at any time
	std::atomic<int> state{IDLE};
	std::atomic<int64_t> framesOut{0}, clipped{0}, dropouts{0};
	std::atomic<int> outRate{0};
	std::atomic<float> peakDb{-120.f}, limitDb{0.f}, clipShare{0.f};

	SinkEngine() : ring(RING) {}
	~SinkEngine() { stop(); if (worker.joinable()) worker.join(); }

	void push(Cx x) {
		if (!accepting.load(std::memory_order_relaxed)) return;
		int64_t w = wr.load(std::memory_order_relaxed);
		if (w - rd.load(std::memory_order_acquire) >= RING - 1) return;
		ring[w & (RING - 1)] = x;
		wr.store(w + 1, std::memory_order_release);
	}
	bool active() const { int s = state; return s == WAITING || s == RUNNING || s == STOPPING; }
	void start() {
		if (active()) return;
		if (worker.joinable()) worker.join();
		quit = false;
		framesOut = clipped = dropouts = 0;
		peakDb = -120.f;
		limitDb = clipShare = 0.f;
		held = 1.f;
		rd = wr.load();
		setText("");
		state = WAITING;
		worker = std::thread([this]() { this->run(); });
	}
	void stop() { quit = true; }
	std::string text() { std::lock_guard<std::mutex> l(m); return message; }
	std::string fileName() { std::lock_guard<std::mutex> l(m); return file; }
	double seconds() const { int r = outRate; return r ? double(framesOut) / r : 0.0; }

	/** Red Pitaya boards get their address from Internet Sharing; the lease file names them rp-xxxxxx. */
	static std::string findBoard() {
		std::ifstream f("/private/var/db/dhcpd_leases");
		std::string line;
		bool ours = false;
		while (std::getline(f, line)) {
			if (line.find("name=rp-") != std::string::npos) ours = true;
			size_t p = line.find("ip_address=");
			if (ours && p != std::string::npos) return line.substr(p + 11);
			if (line.find('}') != std::string::npos) ours = false;
		}
		return "";
	}

private:
	static const int RING = 1 << 20;
	std::vector<Cx> ring;
	std::atomic<int64_t> wr{0}, rd{0};
	std::atomic<bool> accepting{false}, quit{false};
	std::thread worker;
	std::mutex m;
	std::string message, file;
	Resampler rs;
	float rsRate = 0.f;
	int rsOut = 0;
	double baseRatio = 1.0;

	void setText(const std::string& s) { std::lock_guard<std::mutex> l(m); message = s; }
	void fail(const std::string& s) { setText(s); state = FAILED; }
	static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
	int64_t fill() const { return wr.load(std::memory_order_acquire) - rd.load(std::memory_order_relaxed); }

	void tuneResampler(int out) {
		float r = engineRate;
		if (r != rsRate || out != rsOut) {
			rs.configure(r, out);
			baseRatio = rs.ratio;
			rsRate = r;
			rsOut = out;
		}
	}
	float held = 1.f;  // limiter gain
	/** Peak meter and limiter: drops at once, comes back over two seconds. */
	void guard(Cx* y, int n, int rate) {
		bool on = limiter, whole = target == FL2000;  // one real carrier peaks at |z|, two converters at I or Q
		float back = 1.f / (2.f * rate), peak = 0.f, low = 1.f;
		int over = 0;
		for (int k = 0; k < n; k++) {
			float p = whole ? std::sqrt(y[k].i * y[k].i + y[k].q * y[k].q) : std::max(std::fabs(y[k].i), std::fabs(y[k].q));
			peak = std::max(peak, p);
			over += p > 1.f;
			if (on) {
				held += (1.f - held) * back;
				if (p * held > 0.95f) held = 0.95f / p;
				y[k].i *= held;
				y[k].q *= held;
				low = std::min(low, held);
			}
		}
		float db = 20.f * std::log10(peak + 1e-6f), was = peakDb;
		peakDb = db > was ? db : was + (db - was) * std::min(1.f, 1.5f * n / rate);
		limitDb = on ? 20.f * std::log10(low) : 0.f;
		clipShare = clipShare + ((on ? 0.f : float(over) / n) - clipShare) * std::min(1.f, 1.5f * n / rate);
	}
	void resample(Cx* y, int n, float g0, float g1) {
		int64_t r = rd.load(std::memory_order_relaxed);
		for (int k = 0; k < n; k++) {
			Cx v = rs.step([&]() { return ring[r++ & (RING - 1)]; });
			float g = g0 + (g1 - g0) * k / n;
			y[k] = Cx(v.i * g, v.q * g);
		}
		rd.store(r, std::memory_order_release);
	}

	void run() {
		// a vanished receiver must be an error code here, not a signal that kills the host
		sigset_t s;
		sigemptyset(&s);
		sigaddset(&s, SIGPIPE);
		pthread_sigmask(SIG_BLOCK, &s, NULL);
		rsRate = 0.f;
		if (target == FILE_WAV) runFile();
		else runLive();
		accepting = false;
		if (state != FAILED) state = IDLE;
	}

	// ---------------------------------------------------------------- file
	static void put32(uint8_t* p, uint32_t v) { for (int n = 0; n < 4; n++) p[n] = uint8_t(v >> (8 * n)); }
	static void put64(uint8_t* p, uint64_t v) { for (int n = 0; n < 8; n++) p[n] = uint8_t(v >> (8 * n)); }
	static const int HEAD = 80;
	/** Plain WAV up to 4 GB, RF64 above: the space for the long sizes is reserved from the start. */
	static void header(std::FILE* f, int rate, uint64_t bytes) {
		uint8_t h[HEAD] = {0};
		bool big = bytes + HEAD > 0xFFFFFFF0ull;
		memcpy(h, big ? "RF64" : "RIFF", 4);
		put32(h + 4, big ? 0xFFFFFFFFu : uint32_t(bytes + HEAD - 8));
		memcpy(h + 8, "WAVE", 4);
		memcpy(h + 12, big ? "ds64" : "JUNK", 4);
		put32(h + 16, 28);
		if (big) { put64(h + 20, bytes + HEAD - 8); put64(h + 28, bytes); put64(h + 36, bytes / 4); }
		memcpy(h + 48, "fmt ", 4);
		put32(h + 52, 16);
		h[56] = 1; h[58] = 2;
		put32(h + 60, uint32_t(rate));
		put32(h + 64, uint32_t(rate) * 4);
		h[68] = 4; h[70] = 16;
		memcpy(h + 72, "data", 4);
		put32(h + 76, big ? 0xFFFFFFFFu : uint32_t(bytes));
		std::fseek(f, 0, SEEK_SET);
		std::fwrite(h, 1, HEAD, f);
		std::fseek(f, 0, SEEK_END);
	}
	void runFile() {
		int rate = fileRate;
		outRate = rate;
		char stamp[64];
		time_t t = time(NULL);
		struct tm tmv;
		localtime_r(&t, &tmv);
		strftime(stamp, sizeof stamp, "%Y-%m-%d_%H%M%S", &tmv);
		std::string path = folder + "/ether_" + stamp + "_fs" + std::to_string(rate) + ".wav";
		std::FILE* f = std::fopen(path.c_str(), "wb");
		if (!f) { fail("Cannot write to this folder"); return; }
		{ std::lock_guard<std::mutex> l(m); file = path; }
		header(f, rate, 0);
		tuneResampler(rate);
		accepting = true;
		state = RUNNING;
		const int N = 2048;
		std::vector<Cx> y(N);
		std::vector<int16_t> pcm(2 * N);
		int64_t frames = 0, saved = 0, clips = 0;
		bool ok = true;
		while (ok) {
			tuneResampler(rate);
			if (quit) accepting = false;
			int n = N;
			int64_t have = fill();
			if (have < int64_t(N * rs.ratio) + 2) {
				if (!quit) { nap(4); continue; }
				n = int((have - 1) / rs.ratio);  // last piece
				if (n <= 0) break;
			}
			float g = level;
			resample(y.data(), n, g, g);
			guard(y.data(), n, rate);
			for (int k = 0; k < n; k++) {
				float a = y[k].i * 32767.f, b = y[k].q * 32767.f;
				if (std::fabs(a) > 32767.f || std::fabs(b) > 32767.f) clips++;
				pcm[2 * k] = int16_t(std::lrint(std::max(-32767.f, std::min(32767.f, a))));
				pcm[2 * k + 1] = int16_t(std::lrint(std::max(-32767.f, std::min(32767.f, b))));
			}
			ok = std::fwrite(pcm.data(), 4, n, f) == size_t(n);
			frames += n;
			framesOut = frames;
			clipped = clips;
			if (frames - saved > 2 * rate) {  // a crash costs two seconds at most
				header(f, rate, uint64_t(frames) * 4);
				std::fflush(f);
				saved = frames;
			}
		}
		header(f, rate, uint64_t(frames) * 4);
		ok = (std::fclose(f) == 0) && ok;
		if (!ok) fail("Disk is full");
	}

	// ---------------------------------------------------------------- hardware
	static void quiet(int fd) {
#ifdef SO_NOSIGPIPE
		int one = 1;
		setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
		fcntl(fd, F_SETFD, FD_CLOEXEC);
		fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	}
	bool sendAll(int fd, const void* data, size_t bytes) {
		const char* p = (const char*) data;
		int stalled = 0;
		while (bytes) {
			ssize_t n = ::send(fd, p, bytes, 0);
			if (n > 0) { p += n; bytes -= size_t(n); stalled = 0; continue; }
			if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return false;
			struct pollfd q = {fd, POLLOUT, 0};
			poll(&q, 1, 100);
			if (++stalled > (quit ? 3 : 50)) return false;
		}
		return true;
	}
	int connectTo(const std::string& h, int port) {
		struct addrinfo hint, *res = NULL;
		memset(&hint, 0, sizeof hint);
		hint.ai_family = AF_INET;
		hint.ai_socktype = SOCK_STREAM;
		if (getaddrinfo(h.c_str(), std::to_string(port).c_str(), &hint, &res) != 0 || !res) return -1;
		int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
		quiet(fd);
		int r = ::connect(fd, res->ai_addr, res->ai_addrlen);
		freeaddrinfo(res);
		if (r != 0) {
			struct pollfd q = {fd, POLLOUT, 0};
			int err = 1;
			socklen_t l = sizeof err;
			if (errno != EINPROGRESS || poll(&q, 1, 2500) <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l) != 0 || err) { close(fd); return -1; }
		}
		return fd;
	}
	int waitForBridge() {
		int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		quiet(s);
		struct sockaddr_in a;
		memset(&a, 0, sizeof a);
		a.sin_family = AF_INET;
		a.sin_port = htons(uint16_t(fl2kPort));
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // this computer only
		if (bind(s, (struct sockaddr*) &a, sizeof a) != 0 || listen(s, 1) != 0) {
			close(s);
			fail("Port is busy: another SINK is running");
			return -1;
		}
		setText("Waiting for fl2000-bridge");
		int fd = -1;
		while (!quit && fd < 0) {
			struct pollfd q = {s, POLLIN, 0};
			if (poll(&q, 1, 100) > 0) fd = accept(s, NULL, NULL);
		}
		close(s);
		if (fd >= 0) quiet(fd);
		return fd;
	}
	void runLive() {
		bool rp = target == RED_PITAYA;
		std::vector<int> data, ctrl;
		int rate = 1000000, code = 0;
		if (rp) {
			std::string h = host.empty() ? findBoard() : host;
			if (h.empty()) { fail("Red Pitaya not found: set its address"); return; }
			static const int rates[6] = {20000, 50000, 100000, 250000, 500000, 1250000};
			code = 5;
			for (int n = 5; n >= 0; n--) if (rates[n] >= engineRate * 0.99f) code = n;
			rate = rates[code];
			setText("Connecting to " + h);
			for (int o = 0; o < 2; o++) {
				if (!(outputs >> o & 1)) continue;
				int c = connectTo(h, rpPort + o);
				int d = c < 0 ? -1 : connectTo(h, rpPort + o);
				uint32_t two = 2, three = 3;
				if (d >= 0) { data.push_back(d); ctrl.push_back(c); }
				else if (c >= 0) close(c);
				if (d < 0 || !sendAll(c, &two, 4) || !sendAll(d, &three, 4)) {
					closeAll(data, ctrl);
					fail("No answer from " + h + ": is sdr_transceiver on?");
					return;
				}
				uint32_t cmd = 1u << 28 | uint32_t(code);
				sendAll(c, &cmd, 4);
			}
		}
		else {
			int fd = waitForBridge();
			if (fd < 0) return;
			data.push_back(fd);
			int buf = 1 << 20;
			setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf, sizeof buf);
		}
		outRate = rate;
		setText("");
		tuneResampler(rate);
		rd = wr.load();
		accepting = true;

		const int N = rate / 100;  // 10 ms
		std::vector<Cx> y(N);
		std::vector<int8_t> bytes(rp ? 0 : N * 10);
		ByteCarrier carrier;
		double tuned = -1.0, smooth = 0.0;
		float gain = 0.f;
		bool primed = false, ok = true;
		int64_t clips = 0;
		int ending = 0;
		const auto began = std::chrono::steady_clock::now();
		while (ok) {
			tuneResampler(rate);
			double want = 0.2 * rsRate;  // keep a fifth of a second in hand
			if (!primed) {
				// the first second is silence: it fills the buffers of the cable, the bridge and the adapter
				bool settled = std::chrono::steady_clock::now() - began > std::chrono::milliseconds(1000);
				if (settled && fill() >= want) { rd = wr.load() - int64_t(want); primed = true; smooth = 0.0; state = RUNNING; }
				else if (quit) break;
			}
			// the sound card and the converter have different clocks: follow slowly, by less than 0.1 %
			double e = (fill() - want) / want;
			if (primed && e > 3.0) { rd = wr.load() - int64_t(want); dropouts++; e = 0; }
			smooth += 0.002 * (e - smooth);
			rs.ratio = baseRatio * (1.0 + 0.001 * std::max(-1.0, std::min(1.0, smooth)));

			float goal = (quit || !primed) ? 0.f : level.load();
			float next = gain + std::max(-0.03f, std::min(0.03f, goal - gain));
			if (primed && fill() >= int64_t(N * rs.ratio) + 2) {
				resample(y.data(), N, gain, next);
				guard(y.data(), N, rate);
			}
			else {
				std::fill(y.begin(), y.end(), Cx());
				if (primed) { dropouts++; primed = false; }
				next = 0.f;
			}
			gain = next;
			if (quit && gain == 0.f && ++ending > 5) break;

			double f = center;
			if (rp) {
				if (f != tuned) {
					tuned = f;
					uint32_t cmd = uint32_t(std::lrint(f)) & 0x0FFFFFFF;
					for (int c : ctrl) sendAll(c, &cmd, 4);
				}
				for (Cx& v : y) {
					if (std::fabs(v.i) > 0.999f || std::fabs(v.q) > 0.999f) clips++;
					v.i = std::max(-0.999f, std::min(0.999f, v.i));
					v.q = std::max(-0.999f, std::min(0.999f, v.q));
				}
				for (int d : data) ok = ok && sendAll(d, y.data(), y.size() * sizeof(Cx));
			}
			else {
				carrier.setFreq(f);
				clips += carrier.run(y.data(), N, bytes.data());
				ok = sendAll(data[0], bytes.data(), bytes.size());
			}
			clipped = clips;
			if (primed) framesOut += N;
		}
		accepting = false;
		closeAll(data, ctrl);
		if (!ok && !quit) fail(rp ? "Connection to the board is lost" : "FL2000 bridge has gone");
	}
	static void closeAll(std::vector<int>& a, std::vector<int>& b) {
		for (int f : a) close(f);
		for (int f : b) close(f);
	}
};

}}  // namespace iq::baseband
