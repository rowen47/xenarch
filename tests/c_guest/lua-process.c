#include <signal.h>
#include <time.h>

static void interrupt(int sig)
{
    (void)sig;
}

int main(void)
{
    struct timespec time;
    if (clock_gettime(CLOCK_REALTIME, &time) || time.tv_sec <= 0 ||
        time.tv_nsec < 0 || time.tv_nsec >= 1000000000)
        return 1;

    struct sigaction action = {.sa_handler = interrupt, .sa_flags = SA_RESTART}, prior, current;
    if (sigemptyset(&action.sa_mask) || sigaddset(&action.sa_mask, SIGUSR1) ||
        sigaction(SIGINT, &action, &prior) || sigaction(SIGINT, 0, &current) ||
        current.sa_handler != interrupt || !(current.sa_flags & SA_RESTART) ||
        sigismember(&current.sa_mask, SIGUSR1) != 1 || sigaction(SIGINT, &prior, 0))
        return 2;

    sigset_t set, old, actual;
    if (sigemptyset(&set) || sigaddset(&set, SIGINT) || sigaddset(&set, SIGSTOP) ||
        sigprocmask(SIG_BLOCK, &set, &old) || sigprocmask(SIG_SETMASK, 0, &actual) ||
        sigismember(&actual, SIGINT) != 1 || sigismember(&actual, SIGSTOP) != 0 ||
        sigprocmask(SIG_UNBLOCK, &set, 0) || sigprocmask(SIG_SETMASK, 0, &actual) ||
        sigismember(&actual, SIGINT) != 0 || sigprocmask(SIG_SETMASK, &old, 0))
        return 3;
    return 0;
}
