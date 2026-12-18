// stadium360: sem spdlog; as macros de log do Fast3D vão para o log do título (xsdk_log_write), via std::format.
#pragma once
#include <format>
#include <string>
#include "xsdk/log.h"
#define STADIUM360_LOG(nivel, ...) xsdk_log_write("fast3d %s: %s", nivel, std::format(__VA_ARGS__).c_str())
#define SPDLOG_TRACE(...) ((void)0)
#define SPDLOG_DEBUG(...) ((void)0)
#define SPDLOG_INFO(...) STADIUM360_LOG("info", __VA_ARGS__)
#define SPDLOG_WARN(...) STADIUM360_LOG("aviso", __VA_ARGS__)
#define SPDLOG_ERROR(...) STADIUM360_LOG("erro", __VA_ARGS__)
#define SPDLOG_CRITICAL(...) STADIUM360_LOG("crítico", __VA_ARGS__)
