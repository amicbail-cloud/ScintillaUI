#pragma once
#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include <Windows.h>
#include <PrismaUI_F4_API.h>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include "../../ae/AeRuntime.h"
#include "Core.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

static_assert(static_cast<unsigned>(PRISMA_UI_API::InterfaceVersion::V12) == 139,
              "Use the ABI-safe PrismaUI 2.1.1 mod-root header, not its old F4SE/plugins copy");

namespace Scintilla::Plugin {
using API = PRISMA_UI_API::IVPrismaUI12;

struct PluginOptions { bool live = true; };

extern API* api;  // null without PrismaUI: everything works but the marker is not drawn
extern PrismaView g_view;
extern bool domReady, session;
extern PluginOptions options;

bool ViewValid();
void Guard(const std::function<void()>& task) noexcept;
bool BlockingMenu();
void Later(std::function<void()> task);  // on the game's main thread
Scintilla::Ini ReadIni(const std::filesystem::path& path);
void Configure();  // reads every setting again
}
