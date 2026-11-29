#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>

namespace thief {
int runDesktopCracktro(const wchar_t* assets,unsigned long launcherPid);
class Cracktro2 {
public:
 explicit Cracktro2(const std::filesystem::path& assets);
 ~Cracktro2();
 const uint32_t* render(double seconds);
 void startMusic();
 void stopMusic();
 static constexpr unsigned width=640, height=480;
private:
 struct Impl;
 std::unique_ptr<Impl> p;
};
}
