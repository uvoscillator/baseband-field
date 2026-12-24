// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Everything that differs between macOS, Linux and Windows. System headers stay in platform.cpp:
// windows.h defines macros that would break the rest of the code. All paths are UTF-8.
#pragma once
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

namespace iq { inline namespace baseband { namespace sys {

/** Maps a whole file for reading. Returns an error message, empty on success. */
std::string mapFile(const std::string& path, const uint8_t** data, size_t* size);
void unmapFile(const uint8_t* data, size_t size);

std::FILE* openFile(const std::string& path, bool write);
/** To the end of a file of any length: a plain fseek() counts in 32 bits on Windows. */
void seekEnd(std::FILE* f);
std::tm localTime(std::time_t t);

typedef std::intptr_t Socket;
static const Socket NO_SOCKET = -1;
/** A vanished receiver must be an error code on this thread, not a signal that kills the host. */
void networkThread();
Socket connectTo(const std::string& host, int port, int ms);
/** Listens on this computer only. */
Socket listenLocal(int port);
/** Waits up to `ms` for a visitor. */
Socket acceptFrom(Socket s, int ms);
/** Bytes sent; 0 if the other side was not ready within `ms`; -1 if it is gone. */
int sendSome(Socket s, const char* data, size_t bytes, int ms);
void sendBuffer(Socket s, int bytes);
void closeSocket(Socket s);

}}}  // namespace iq::baseband::sys
