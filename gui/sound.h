// Plays what the loudspeakers of a circuit emit. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>

class Sound {
  public:
    ~Sound();
    void add(const std::string &speaker, const std::string &samples); // 16 bits, 48000 for each simulated second
    void silence();
    bool broken() const { return broken_; } // this computer has no sound

  private:
    void play();

    std::thread thread_;
    std::mutex mutex_; // guards everything below
    std::condition_variable wake_;
    std::map<std::string, std::deque<float>> queues_;
    bool quit_ = false, broken_ = false;
};
