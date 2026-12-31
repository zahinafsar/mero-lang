#pragma once

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <string>
#include <string_view>

namespace trust {

std::wstring wideText(std::string_view text);
std::string plainText(std::wstring_view text);
std::string plainPath(std::wstring_view text);
int errorCodeOf(DWORD problem);
bool failWindows();
bool failSocket();
void openConsole();
void startSockets();

}

#endif
