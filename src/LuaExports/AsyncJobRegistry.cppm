export module vf.LuaExports.AsyncJobRegistry;

import std.compat;

export {

namespace VF::LuaExports {

// The editor thread owns live handles. The cleanup thread joins retired jobs
// without holding the queue lock. Registry teardown drains both sets of jobs.
template <typename JobT>
class JobRegistry {
  struct Entry {
    int id;
    std::unique_ptr<JobT> job;
  };
  using Jobs = std::list<Entry>;

 public:
  inline ~JobRegistry() {
    cancelAll();
    if (!cleaner_.joinable()) return;
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_one();
    cleaner_.join();
  }

  inline int create(std::unique_ptr<JobT> job) {
    if (!cleaner_.joinable()) cleaner_ = std::thread([this] { clean(); });
    const int id = ++next_id_;
    live_.push_back({id, std::move(job)});
    return id;
  }

  inline bool running(int id) const {
    auto it = std::ranges::find(live_, id, &Entry::id);
    return it != live_.end() && !it->job->ready();
  }

  inline std::unique_ptr<JobT> take(int id) {
    auto it = std::ranges::find(live_, id, &Entry::id);
    if (it == live_.end()) return nullptr;
    auto job = std::move(it->job);
    live_.erase(it);
    return job;
  }

  inline bool cancel(int id) {
    auto it = std::ranges::find(live_, id, &Entry::id);
    if (it == live_.end()) return false;
    it->job->cancel();
    {
      std::lock_guard lock(mutex_);
      retired_.splice(retired_.end(), live_, it);
    }
    wake_.notify_one();
    return true;
  }

  inline void cancelAll() {
    if (live_.empty()) return;
    for (auto& entry : live_) entry.job->cancel();
    {
      std::lock_guard lock(mutex_);
      retired_.splice(retired_.end(), live_);
    }
    wake_.notify_one();
  }

 private:
  inline void clean() {
    for (;;) {
      Jobs batch;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [this] { return stopping_ || !retired_.empty(); });
        if (retired_.empty()) return;
        batch.splice(batch.end(), retired_);
      }
    }
  }

  Jobs live_;
  int next_id_ = 0;
  std::mutex mutex_;
  std::condition_variable wake_;
  Jobs retired_;
  bool stopping_ = false;
  std::thread cleaner_;
};

}  // namespace VF::LuaExports

}  // export
