// Stands in for rclone where a test needs a mount or a transfer that stays up.
//   mount KEY                     runs until KEY.quit appears, a minute at most
//   rc vfs/queue --rc-addr KEY    prints KEY.queue
//   rc core/quit --rc-addr KEY    makes KEY.quit
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char **argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.size() < 2) {
    return 2;
  }
  if (args[0] != "rc") {
    for (int i = 0; i < 600; ++i) {
      if (std::ifstream(args[1] + ".quit")) {
        return 0;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return 0;
  }
  const auto flag = std::find(args.begin(), args.end(), "--rc-addr");
  if (flag == args.end() || flag + 1 == args.end()) {
    return 2;
  }
  const std::string key = *(flag + 1);
  if (args[1] == "core/quit") {
    std::ofstream(key + ".quit") << "quit";
    return 0;
  }
  std::ifstream queue(key + ".queue");
  if (!queue) {
    return 1;
  }
  std::cout << queue.rdbuf();
  return 0;
}
