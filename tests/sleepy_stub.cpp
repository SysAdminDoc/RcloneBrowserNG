// A stand-in for the rclone binary that starts successfully, ignores its
// arguments, serves nothing, and stays alive well past the RC startup budget.
// async_helpers_test points the app at this to prove that bringing the rcd
// daemon up hands control back to the event loop instead of waiting.
//
// Given "lsjson", it acts as an FTP server that refuses MLSD for the login
// folder ("remote:") and lists the server root ("remote:/"), the way some NAS
// FTP servers answer (kapitainsky#119).
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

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
  std::this_thread::sleep_for(std::chrono::seconds(11));
  return 0;
}
