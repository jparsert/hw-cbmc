#include "candidate.h"

#include <ebmc/ebmc_error.h>

#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>
#ifdef __linux__
#  include <sys/prctl.h>
#  include <sys/wait.h>

#  include <cerrno>
#  include <csignal>
#  include <unistd.h>
#endif

namespace vro
{
bool verify_candidate(
  unsigned ms,
  trialt &r,
  std::ostream &out,
  const std::function<bool()> &check)
{
  if(!ms)
    return check();
#ifndef __linux__
  throw ebmc_errort()
    << "Candidate isolation requires Linux. Use --candidate-ms 0";
#else
  // EBMC and its solver stay in-process in a copy-on-write worker. A
  // monotonic timer covers every induction attempt and model construction.
  // Never unwind through a solver or interrupt a parent-side edit.
  int channel[2];
  if(pipe(channel))
    throw ebmc_errort() << "Cannot create candidate channel";
  out.flush();
  std::cout.flush();
  const auto parent = getpid();
  const auto pid = fork();
  if(pid < 0)
  {
    close(channel[0]);
    close(channel[1]);
    throw ebmc_errort() << "Cannot fork candidate worker";
  }
  if(!pid)
  {
    close(channel[0]);
    if(prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent)
      _exit(2);
    // Keep SIGALRM available to solver backends.
    timer_t timer;
    sigevent ev{};
    ev.sigev_notify = SIGEV_SIGNAL;
    ev.sigev_signo = SIGUSR2;
    itimerspec spec{};
    spec.it_value.tv_sec = ms / 1000;
    spec.it_value.tv_nsec = (ms % 1000) * 1000000L;
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR2);
    if(
      signal(SIGUSR2, SIG_DFL) == SIG_ERR ||
      sigprocmask(SIG_UNBLOCK, &mask, nullptr) ||
      timer_create(CLOCK_MONOTONIC, &ev, &timer) ||
      timer_settime(timer, 0, &spec, nullptr))
      _exit(2);
    try
    {
      const bool proved = check();
      out.flush();
      std::ostringstream data;
      data << std::setprecision(17) << proved << ' ' << std::quoted(r.outcome)
           << ' ' << std::quoted(r.proof_method) << ' ' << std::quoted(r.signal)
           << ' ' << std::quoted(r.difference) << ' ' << bool(r.frame) << ' '
           << r.frame.value_or(0);
      for(const auto *stage : {&r.context, &r.equivalence})
      {
        data << ' ' << stage->size();
        for(const auto &a : *stage)
          data << ' ' << a.depth << ' ' << std::quoted(a.status) << ' '
               << a.wall_seconds;
      }
      const auto bytes = data.str();
      for(std::size_t offset = 0; offset < bytes.size();)
      {
        const auto n =
          write(channel[1], bytes.data() + offset, bytes.size() - offset);
        if(n < 0 && errno == EINTR)
          continue;
        if(n <= 0)
          _exit(2);
        offset += n;
      }
      _exit(0);
    }
    catch(const ebmc_errort &e)
    {
      std::cerr << e.what() << std::endl;
    }
    catch(...)
    {
      std::cerr << "Candidate verification exception" << std::endl;
    }
    _exit(2);
  }
  close(channel[1]);
  std::string bytes;
  char buffer[4096];
  for(;;)
  {
    auto n = read(channel[0], buffer, sizeof(buffer));
    if(n < 0 && errno == EINTR)
      continue;
    if(n <= 0)
      break;
    bytes.append(buffer, n);
  }
  close(channel[0]);
  int status;
  while(waitpid(pid, &status, 0) < 0)
    if(errno != EINTR)
      throw ebmc_errort() << "Cannot reap candidate";
  if(WIFSIGNALED(status) && WTERMSIG(status) == SIGUSR2)
  {
    r.outcome = "candidate_timeout";
    out << "Candidate timeout after " << ms << " ms\n";
    return false;
  }
  if(!WIFEXITED(status) || WEXITSTATUS(status) != 0)
    throw ebmc_errort() << "Candidate worker failed for " << r.edit.target;
  std::istringstream data(bytes);
  bool proved = false, frame = false;
  std::size_t index = 0;
  data >> proved >> std::quoted(r.outcome) >> std::quoted(r.proof_method) >>
    std::quoted(r.signal) >> std::quoted(r.difference) >> frame >> index;
  if(frame)
    r.frame = index;
  for(auto *stage : {&r.context, &r.equivalence})
  {
    std::size_t count = 0;
    data >> count;
    if(count > 128)
      throw ebmc_errort() << "Invalid attempt count";
    stage->resize(count);
    for(auto &a : *stage)
      data >> a.depth >> std::quoted(a.status) >> a.wall_seconds;
  }
  if(
    !data ||
    (proved &&
     (r.context.empty() || r.context.back().status != "PROVED" ||
      r.equivalence.empty() || r.equivalence.back().status != "PROVED")))
    throw ebmc_errort() << "Incomplete candidate proof response";
  return proved;
#endif
}
} // namespace vro
