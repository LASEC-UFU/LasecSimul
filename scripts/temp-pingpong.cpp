// Ida e volta entre dois processos por eventfd + poll: o piso do sincronismo Core <-> QEMU nesta maquina.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/wait.h>
#include <unistd.h>
int main() {
    int a = eventfd(0, 0), b = eventfd(0, 0); uint64_t v = 1; const int n = 20000;
    auto wait = [](int fd) { pollfd p{fd, POLLIN, 0}; uint64_t x; poll(&p, 1, -1); (void)!read(fd, &x, 8); };
    if (fork() == 0) { for (int i = 0; i < n; ++i) { wait(a); (void)!write(b, &v, 8); } _exit(0); }
    auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) { (void)!write(a, &v, 8); wait(b); }
    std::printf("ida e volta eventfd: %.1f us\n", std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count() / n);
    ::wait(nullptr);
}
