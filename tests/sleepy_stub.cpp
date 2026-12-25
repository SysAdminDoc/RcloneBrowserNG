// A stand-in for the rclone binary that starts, prints a line and serves
// nothing. async_helpers_test points the app at it to prove that bringing the
// rcd daemon up hands control back to the event loop instead of waiting.
//
// SLEEPY_STUB_SECONDS is how long it stays up, by default well past the RC
// startup budget. With SLEEPY_STUB_RCLONE set it then runs that rclone with
// its own arguments, a daemon that is slow to come up.
//
// Given "lsjson", it acts as an FTP server that refuses MLSD for the login
// folder ("remote:") and lists the server root ("remote:/"), the way some NAS
// FTP servers answer (kapitainsky#119).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

int main(int argc, char **argv) {
  bool lsjson = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "lsjson") == 0) {
      lsjson = true;
    }
  }
  if (lsjson && argc > 1) {
    // "remote:" (or "remote:.") is the login folder, which is refused.
    // "remote:/" lists one folder, and every other folder is empty.
    const char *target = argv[argc - 1];
    const char *colon = std::strchr(target, ':');
    const char *path = colon ? colon + 1 : target;
    if (path[0] == '\0' || std::strcmp(path, ".") == 0) {
      std::fprintf(stderr, "ERROR : : error listing: 500 MLSD command not "
                           "understood\n");
      return 3;
    }
    if (std::strcmp(path, "/") == 0) {
      std::printf("[\n{\"Path\":\"pub\",\"Name\":\"pub\",\"Size\":-1,"
                  "\"ModTime\":\"2024-01-01T00:00:00Z\",\"IsDir\":true}\n]\n");
      return 0;
    }
    std::printf("[]\n");
    return 0;
  }

  std::puts("the sleepy stub is up");
  std::fflush(stdout);
  const char *seconds = std::getenv("SLEEPY_STUB_SECONDS");
  std::this_thread::sleep_for(
      std::chrono::seconds(seconds ? std::atoi(seconds) : 60));

  const char *rclone = std::getenv("SLEEPY_STUB_RCLONE");
  if (!rclone) {
    return 0;
  }
  std::vector<char *> args(argv, argv + argc);
  args.push_back(nullptr);
#if defined(_WIN32)
  // _spawnv joins the arguments with spaces and quotes none of them.
  std::vector<std::string> quoted;
  for (int i = 0; i < argc; i++) {
    quoted.push_back("\"" + std::string(argv[i]) + "\"");
  }
  for (int i = 0; i < argc; i++) {
    args[i] = &quoted[i][0];
  }
  return static_cast<int>(_spawnv(_P_WAIT, rclone, args.data()));
#else
  execv(rclone, args.data());
  return 1;
#endif
}
