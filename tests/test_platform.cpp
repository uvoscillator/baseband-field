// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Files and network on macOS, Linux and Windows. Does not need Rack:
//   g++ -std=c++11 -O2 -municode -static tests/test_platform.cpp src/platform.cpp -lws2_32   (Windows, MSYS2)
//   g++ -std=c++11 -O2 tests/test_platform.cpp src/platform.cpp -lpthread                    (Linux, macOS)
#include <algorithm>
#include <cmath>
#include "../src/sink_engine.hpp"
#include "../src/wav.hpp"
#if defined _WIN32
	#include <direct.h>
	#include <winsock2.h>
	#include <windows.h>
	static void makeDir(const wchar_t* w, const char*) { _wmkdir(w); }
	static int receive(iq::sys::Socket s, char* p, int n) { return recv(SOCKET(s), p, n, 0); }
#else
	#include <sys/socket.h>
	#include <sys/stat.h>
	static void makeDir(const wchar_t*, const char* c) { mkdir(c, 0777); }
	static int receive(iq::sys::Socket s, char* p, int n) { return int(recv(int(s), p, size_t(n), 0)); }
#endif

static int fails = 0;
static void check(const char* n, bool ok, double v = 0) { std::printf("%s  %-58s %g\n", ok ? "ok  " : "FAIL", n, v); std::fflush(stdout); if (!ok) fails++; }
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

/** A 60 kHz tone at 384 kHz, arriving in bursts like from a sound card. */
struct Feeder {
	std::atomic<bool> stop{false};
	std::thread t;
	Feeder(iq::SinkEngine& e) {
		e.engineRate = 384000.f;
		t = std::thread([this, &e]() {
			double t0 = now();
			int64_t n = 0;
			while (!stop) {
				for (int64_t due = int64_t((now() - t0) * 384000); n < due; n++) {
					double a = 2 * iq::PI * std::fmod(60000.0 / 384000.0 * double(n), 1.0);
					e.push(iq::Cx(float(0.5 * std::cos(a)), float(0.5 * std::sin(a))));
				}
				nap(3);
			}
		});
	}
	~Feeder() { stop = true; t.join(); }
};

/** Reads whatever comes, without blocking for ever. */
static int64_t drain(iq::sys::Socket s, double seconds, std::vector<char>* keep = nullptr) {
	std::vector<char> b(1 << 18);
	int64_t total = 0;
	for (double end = now() + seconds; now() < end;) {
		int n = receive(s, b.data(), int(b.size()));
		if (n > 0) { total += n; if (keep && keep->size() < (1u << 22)) keep->insert(keep->end(), b.begin(), b.begin() + n); }
		else nap(1);
	}
	return total;
}
static bool waitFor(iq::SinkEngine& e, int state, int ms) { for (; ms > 0 && e.state != state; ms -= 10) nap(10); return e.state == state; }

#if defined _WIN32
int wmain() {
#else
int main() {
#endif
	namespace sys = iq::sys;
	sys::networkThread();
	const std::string dir = "\xD1\x8D\xD1\x84\xD0\xB8\xD1\x80 test";  // a Cyrillic folder name with a space
	makeDir(L"\x44d\x444\x438\x440 test", dir.c_str());

	{ std::FILE* f = sys::openFile(dir + "/\xD0\xB0.txt", true); bool ok = f; if (f) { ok = std::fputs("abc\n", f) >= 0; std::fclose(f); }
	  char b[8] = {0}; f = sys::openFile(dir + "/\xD0\xB0.txt", false); if (f) { size_t n = std::fread(b, 1, 7, f); std::fclose(f); ok = ok && n == 4 && !memcmp(b, "abc\n", 4); } else ok = false;
	  check("text file with a Cyrillic name, no CR added", ok); }
	{ WavFile w; check("missing file is reported", w.open(dir + "/none.wav") == "Cannot open file"); }
	{ WavFile w; check("short file is reported", w.open(dir + "/\xD0\xB0.txt") == "File is too short"); }

	std::string file;
	{
		iq::SinkEngine e;
		e.target = iq::SinkEngine::FILE_WAV; e.folder = dir; e.fileRate = 333333; e.level = 1.f;
		Feeder f(e);
		e.start(); nap(3000); 
		file = e.fileName();
		{ WavFile w; std::string err = w.open(file); check("file can be read while it is being written", err.empty(), double(w.frames)); }
		e.stop(); waitFor(e, iq::SinkEngine::IDLE, 3000);
		check("recording is finished", e.state == iq::SinkEngine::IDLE, e.state);
	}
	{
		WavFile w;
		std::string err = w.open(file);
		check("recording opens", err.empty() && w.channels == 2 && w.bits == 16 && w.rate == 333333, double(w.frames));
		check("its length is about 3 s", std::fabs(double(w.frames) / 333333 - 3) < 0.4, double(w.frames) / 333333);
		if (err.empty() && w.frames > 200000) {
			double re = 0, im = 0, p = 0; const int N = 100000;
			for (int n = 0; n < N; n++) { iq::Cx x = w.frame(50000 + n); double a = -2 * iq::PI * std::fmod(60000.0 / 333333.0 * n, 1.0);
				re += x.i * cos(a) - x.q * sin(a); im += x.i * sin(a) + x.q * cos(a); p += x.i * x.i + x.q * x.q; }
			check("the tone is at +60 kHz and clean (share of power)", (re * re + im * im) / N / p > 0.999, (re * re + im * im) / N / p);
		}
	}
	{ iq::SinkEngine e; e.target = iq::SinkEngine::FILE_WAV; e.folder = dir + "/no such folder"; e.start(); check("bad folder is reported", waitFor(e, iq::SinkEngine::FAILED, 2000)); }
	{ iq::SinkEngine e; e.target = iq::SinkEngine::RED_PITAYA; e.host = "127.0.0.1"; e.rpPort = 18109; double t = now(); e.start(); check("absent board is reported (seconds)", waitFor(e, iq::SinkEngine::FAILED, 6000), now() - t); }
	{ // Red Pitaya
		sys::Socket l = sys::listenLocal(18111);
		check("listening", l != sys::NO_SOCKET);
		check("a second listener on the same port is refused", sys::listenLocal(18111) == sys::NO_SOCKET);
		iq::SinkEngine e; e.target = iq::SinkEngine::RED_PITAYA; e.host = "127.0.0.1"; e.rpPort = 18111; e.outputs = 1; e.center = 1.07e6; e.level = 1.f;
		Feeder f(e);
		e.start();
		sys::Socket c = sys::acceptFrom(l, 3000), d = sys::acceptFrom(l, 3000);
		check("both connections of the board", c != sys::NO_SOCKET && d != sys::NO_SOCKET);
		std::vector<char> data, ctrl;
		std::thread t([&]() { drain(d, 3.0, &data); });
		drain(c, 3.0, &ctrl); t.join();
		uint32_t w[3] = {0, 0, 0}; if (ctrl.size() >= 12) memcpy(w, ctrl.data(), 12);
		check("commands: transmit, rate 500k, 1.07 MHz", w[0] == 2 && w[1] == (1u << 28 | 4) && w[2] == 1070000, double(ctrl.size()));
		check("samples are flowing", e.state == iq::SinkEngine::RUNNING && data.size() > 1000000, double(data.size()));
		sys::closeSocket(c); sys::closeSocket(d); sys::closeSocket(l);
		check("a vanished board is reported, the host is alive", waitFor(e, iq::SinkEngine::FAILED, 8000));
	}
	{ // FL2000 bridge
		iq::SinkEngine e; e.target = iq::SinkEngine::FL2000; e.fl2kPort = 18120; e.center = 2.1e6;
		Feeder f(e);
		e.start(); nap(200);
		iq::SinkEngine e2; e2.target = iq::SinkEngine::FL2000; e2.fl2kPort = 18120; e2.start();
		check("a busy port is reported", waitFor(e2, iq::SinkEngine::FAILED, 2000));
		sys::Socket s = sys::connectTo("127.0.0.1", 18120, 2000);
		check("bridge connects", s != sys::NO_SOCKET);
		int64_t n = drain(s, 3.0);
		check("million bytes per second (nothing holds this reader back)", n > 25000000, double(n) / 3e6);
		sys::closeSocket(s);
		check("bridge gone is reported, the host is alive", waitFor(e, iq::SinkEngine::FAILED, 8000));
	}
	std::printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails);
	return fails;
}
