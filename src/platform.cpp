// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#if defined _WIN32
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <winsock2.h>
	#include <ws2tcpip.h>
	#include <windows.h>
#else
	#include <cerrno>
	#include <csignal>
	#include <fcntl.h>
	#include <netdb.h>
	#include <netinet/in.h>
	#include <poll.h>
	#include <pthread.h>
	#include <sys/mman.h>
	#include <sys/socket.h>
	#include <sys/stat.h>
	#include <unistd.h>
#endif
#include <algorithm>
#include <cstring>
#include "platform.hpp"

namespace iq { inline namespace baseband { namespace sys {

#if defined _WIN32

static std::wstring wide(const std::string& s) {
	int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), NULL, 0);
	std::wstring w(size_t(std::max(n, 0)), L'\0');
	if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
	return w;
}

std::string mapFile(const std::string& path, const uint8_t** data, size_t* size) {
	HANDLE f = CreateFileW(wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return "Cannot open file";
	LARGE_INTEGER length;
	if (!GetFileSizeEx(f, &length) || length.QuadPart < 44) { CloseHandle(f); return "File is too short"; }
	HANDLE m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
	CloseHandle(f);
	if (!m) return "Cannot map file";
	void* p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
	CloseHandle(m);  // the view keeps the mapping alive
	if (!p) return "Cannot map file";
	*data = (const uint8_t*) p;
	*size = size_t(length.QuadPart);
	return "";
}
void unmapFile(const uint8_t* data, size_t) { UnmapViewOfFile(data); }

std::FILE* openFile(const std::string& path, bool write) { return _wfopen(wide(path).c_str(), write ? L"wb" : L"rb"); }
void seekEnd(std::FILE* f) { _fseeki64(f, 0, SEEK_END); }
std::tm localTime(std::time_t t) {
	std::tm r;
	std::memset(&r, 0, sizeof r);
	localtime_s(&r, &t);
	return r;
}

void networkThread() {
	// once per process and never undone: other plugins and Rack itself use the network too
	static const int started = []() { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }();
	(void) started;
}
static bool wouldBlock() { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR; }
static void quiet(SOCKET s) {
	u_long on = 1;
	ioctlsocket(s, FIONBIO, &on);
	SetHandleInformation((HANDLE) s, HANDLE_FLAG_INHERIT, 0);
}
/** select(), not WSAPoll(): before Windows 10 2004 the latter never reported a refused connection. */
static bool ready(SOCKET s, bool write, int ms) {
	fd_set want, bad;
	FD_ZERO(&want); FD_SET(s, &want);
	FD_ZERO(&bad); FD_SET(s, &bad);
	timeval t;
	t.tv_sec = ms / 1000;
	t.tv_usec = ms % 1000 * 1000;
	return select(0, write ? NULL : &want, write ? &want : NULL, &bad, &t) > 0;
}
void closeSocket(Socket s) { ::closesocket(SOCKET(s)); }

#else

typedef int SOCKET;
static const SOCKET INVALID_SOCKET = -1;

std::string mapFile(const std::string& path, const uint8_t** data, size_t* size) {
	int fd = ::open(path.c_str(), O_RDONLY);
	if (fd < 0) return "Cannot open file";
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size < 44) { ::close(fd); return "File is too short"; }
	void* p = mmap(NULL, size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
	::close(fd);
	if (p == MAP_FAILED) return "Cannot map file";
	*data = (const uint8_t*) p;
	*size = size_t(st.st_size);
	return "";
}
void unmapFile(const uint8_t* data, size_t size) { munmap((void*) data, size); }

std::FILE* openFile(const std::string& path, bool write) { return std::fopen(path.c_str(), write ? "wb" : "rb"); }
void seekEnd(std::FILE* f) { std::fseek(f, 0, SEEK_END); }
std::tm localTime(std::time_t t) {
	std::tm r;
	std::memset(&r, 0, sizeof r);
	localtime_r(&t, &r);
	return r;
}

void networkThread() {
	sigset_t s;
	sigemptyset(&s);
	sigaddset(&s, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &s, NULL);
}
static bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR || errno == EINPROGRESS; }
static void quiet(SOCKET s) {
#ifdef SO_NOSIGPIPE
	int one = 1;
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
	fcntl(s, F_SETFD, FD_CLOEXEC);
	fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
}
static bool ready(SOCKET s, bool write, int ms) {
	struct pollfd q = {s, short(write ? POLLOUT : POLLIN), 0};
	return poll(&q, 1, ms) > 0;
}
void closeSocket(Socket s) { ::close(SOCKET(s)); }

#endif

// ---------------------------------------------------------------- common to all systems

Socket connectTo(const std::string& host, int port, int ms) {
	struct addrinfo hint, *res = NULL;
	std::memset(&hint, 0, sizeof hint);
	hint.ai_family = AF_INET;
	hint.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hint, &res) != 0 || !res) return NO_SOCKET;
	SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
	if (s == INVALID_SOCKET) { freeaddrinfo(res); return NO_SOCKET; }
	quiet(s);
	bool ok = ::connect(s, res->ai_addr, res->ai_addrlen) == 0;
	if (!ok && wouldBlock() && ready(s, true, ms)) {
		int err = 1;
		socklen_t l = sizeof err;
		ok = getsockopt(s, SOL_SOCKET, SO_ERROR, (char*) &err, &l) == 0 && err == 0;
	}
	freeaddrinfo(res);
	if (!ok) { closeSocket(Socket(s)); return NO_SOCKET; }
	return Socket(s);
}

Socket listenLocal(int port) {
	SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
	if (s == INVALID_SOCKET) return NO_SOCKET;
	int one = 1;
#if defined _WIN32
	// on Windows SO_REUSEADDR would let a second SINK steal the port
	setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*) &one, sizeof one);
#else
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
	quiet(s);
	struct sockaddr_in a;
	std::memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons(uint16_t(port));
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (::bind(s, (struct sockaddr*) &a, sizeof a) != 0 || ::listen(s, 1) != 0) { closeSocket(Socket(s)); return NO_SOCKET; }
	return Socket(s);
}

Socket acceptFrom(Socket s, int ms) {
	if (!ready(SOCKET(s), false, ms)) return NO_SOCKET;
	SOCKET c = ::accept(SOCKET(s), NULL, NULL);
	if (c == INVALID_SOCKET) return NO_SOCKET;
	quiet(c);
	return Socket(c);
}

int sendSome(Socket s, const char* data, size_t bytes, int ms) {
	int n = int(::send(SOCKET(s), data, int(std::min<size_t>(bytes, 1 << 20)), 0));
	if (n > 0) return n;
	if (n < 0 && !wouldBlock()) return -1;
	ready(SOCKET(s), true, ms);
	return 0;
}

void sendBuffer(Socket s, int bytes) { setsockopt(SOCKET(s), SOL_SOCKET, SO_SNDBUF, (const char*) &bytes, sizeof bytes); }

}}}  // namespace iq::baseband::sys
