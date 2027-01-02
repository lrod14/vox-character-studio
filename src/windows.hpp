#pragma once

#include <filesystem>
#include <optional>
#include <string>

struct GLFWwindow;
namespace desktop {
namespace fs = std::filesystem;

std::string utf8(const fs::path& path);
std::string fontPath(const char* name);
bool confirmDiscard(GLFWwindow*, const wchar_t* message);
void error(GLFWwindow* window, const std::string& message);
fs::path equipmentFolder();
fs::path preferenceFile();
fs::path chooseFile(GLFWwindow* window, bool save, bool vox = false, bool pair = false, bool piece = false, bool body = false);
std::optional<bool> chooseScale(GLFWwindow* window);
void capture(const fs::path& path, int width, int height);
} // namespace desktop
