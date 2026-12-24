// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Memory-mapped WAV reader: hour-long IQ files are never loaded into RAM as a whole.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dsp_iq.hpp"

inline namespace baseband {

struct WavFile {
	const uint8_t* map = nullptr;
	size_t mapSize = 0;
	const uint8_t* data = nullptr;
	int64_t frames = 0;
	int channels = 0, bits = 0, block = 0;
	bool isFloat = false;
	double rate = 0;
	std::atomic<int64_t> readPos{0};
	std::atomic<bool> running{false};
	std::thread reader;

	WavFile() {}
	WavFile(const WavFile&) = delete;
	~WavFile() {
		running = false;
		if (reader.joinable()) reader.join();
		if (map) munmap((void*) map, mapSize);
	}
	static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
	static uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }

	/** Returns an error message, empty on success. */
	std::string open(const std::string& path) {
		int fd = ::open(path.c_str(), O_RDONLY);
		if (fd < 0) return "Cannot open file";
		struct stat st;
		if (fstat(fd, &st) != 0 || st.st_size < 44) { ::close(fd); return "File is too short"; }
		mapSize = size_t(st.st_size);
		void* m = mmap(NULL, mapSize, PROT_READ, MAP_PRIVATE, fd, 0);
		::close(fd);
		if (m == MAP_FAILED) return "Cannot map file";
		map = (const uint8_t*) m;
		bool rf64 = !memcmp(map, "RF64", 4);
		if ((memcmp(map, "RIFF", 4) && !rf64) || memcmp(map + 8, "WAVE", 4)) return "Not a WAV file";
		int format = 0;
		uint64_t dataSize = 0, ds64 = 0;
		size_t p = 12;
		while (p + 8 <= mapSize) {
			uint64_t size = u32(map + p + 4);
			const uint8_t* body = map + p + 8;
			size_t left = mapSize - p - 8;
			if (!memcmp(map + p, "ds64", 4) && left >= 16)
				ds64 = u32(body + 8) | uint64_t(u32(body + 12)) << 32;
			else if (!memcmp(map + p, "fmt ", 4) && size >= 16 && left >= size) {
				format = u16(body);
				channels = u16(body + 2);
				rate = u32(body + 4);
				bits = u16(body + 14);
				if (format == 0xFFFE && size >= 26) format = u16(body + 24);
			}
			else if (!memcmp(map + p, "data", 4)) {
				data = body;
				dataSize = (size == 0xFFFFFFFFu || size == 0) ? (rf64 && ds64 ? ds64 : left) : size;
				dataSize = std::min<uint64_t>(dataSize, left);
				break;
			}
			p += 8 + size + (size & 1);
		}
		if (!data || !channels) return "No audio data in file";
		isFloat = (format == 3);
		if (!((format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (format == 3 && bits == 32)))
			return "Unsupported WAV format (need PCM 8/16/24/32 or float 32)";
		block = channels * bits / 8;
		frames = int64_t(dataSize / block);
		if (frames < 2 || rate < 1) return "File is empty";
		touch(0);
		running = true;
		reader = std::thread([this]() {
			while (running) {
				touch(readPos);
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
			}
		});
		return "";
	}
	/** Pull about one second from disk ahead of the playhead, so audio never waits for it. */
	void touch(int64_t frame) const {
		volatile uint8_t sink = 0;
		int64_t total = frames * block;
		int64_t from = frame * block;
		for (int64_t n = 0; n < int64_t(rate) * block; n += 4096)
			sink = sink + data[(from + n) % total];
	}
	float sample(const uint8_t* p) const {
		if (isFloat) { float f; memcpy(&f, p, 4); return std::isfinite(f) ? f : 0.f; }
		switch (bits) {
			case 8: return (int(p[0]) - 128) / 128.f;
			case 16: return int16_t(u16(p)) / 32768.f;
			case 24: return int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) / 2147483648.f;
			default: return int32_t(u32(p)) / 2147483648.f;
		}
	}
	iq::Cx frame(int64_t n) const {
		const uint8_t* p = data + n * block;
		return iq::Cx(sample(p), channels > 1 ? sample(p + bits / 8) : 0.f);
	}
};

}  // namespace baseband
